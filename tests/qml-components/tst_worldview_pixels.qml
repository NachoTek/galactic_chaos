import QtQuick
import QtTest
import "../../package/contents/ui/components"
import "../../runtime/viewer" as Viewer
import "fixtures.js" as Fx

Item {
    id: host
    width: 416
    height: 340

    QtObject {
        id: source
        property var frame: null
        property int tick: 0
        // Single-window camera host for the held-Frame animation fixture.
        readonly property bool ready: true
        readonly property bool paused: true
        readonly property point singleWindowHome: Qt.point(960, 540)
        readonly property var counters: null
        readonly property real seekProgress: 0
        // The camera fixture keeps its World and playback state fixed.
        signal seekChanged()
        signal inspectorChanged()
        signal objectsChanged()
        signal statusChanged()
        signal seekingChanged()
        signal speedChanged()
        signal seedChanged()
        function publish(objects, points) {
            const next = { canvasObjects: objects, tick: ++tick }
            if (points !== undefined)
                next.starPoints = points
            frame = next
        }
    }

    component Output: Viewer.ViewerWorldView {
        width: 96
        height: 112
        frameSource: source
        ready: true
        hasView: true
        autoQuality: false
        qualityPin: 0
        viewX: -104
        viewY: -24

        property var completedFrame: null
        onFramePainted: (state, quality) => completedFrame = state
    }

    Output { id: left }
    Output { id: right; x: 196 }
    Output { id: wide; y: 150; width: 192 }

    Component {
        id: singleWindow
        Viewer.SingleWindowView {
            anchors.fill: parent
            world: source
            qualityPin: 0
        }
    }

    TestCase {
        id: test
        name: "WorldViewPixels"
        when: windowShown

        function awaitPaint(output) {
            tryVerify(() => output.completedFrame
                            && output.completedFrame.frame.tick === source.frame.tick)
        }

        // Red identifies the native core, green the Canvas marker. Use the
        // whole mark's weighted center so a subpixel raster can be compared
        // in logical pixels independently of antialiasing and surface scale.
        function center(image, channel, nearX, nearY, radius = 12) {
            let total = 0, sx = 0, sy = 0
            for (let y = Math.floor(nearY) - radius; y < nearY + radius; ++y) {
                for (let x = Math.floor(nearX) - radius; x < nearX + radius; ++x) {
                    const pixel = image.pixel(x, y)
                    const weight = (channel === "red" ? pixel.r : pixel.g) - pixel.b
                    if (weight > 0.22) {
                        total += weight
                        sx += (x + 0.5) * weight
                        sy += (y + 0.5) * weight
                    }
                }
            }
            verify(total > 0, channel + " marker is visible")
            return Qt.point(sx / total, sy / total)
        }

        function checkAlignment(x, y, zoom, width, height, expectedX, expectedY) {
            left.completedFrame = null
            left.viewX = x
            left.viewY = y
            left.viewZoom = zoom
            left.width = width
            left.height = height
            awaitPaint(left)
            compare(left.completedFrame.projection, { x: x, y: y, zoom: zoom,
                                                     width: width, height: height })
            const image = grabImage(left)
            const nativeCenter = center(image, "red", expectedX, expectedY)
            const canvas = center(image, "green", expectedX, expectedY)
            console.log("tick", source.frame.tick, "native", nativeCenter, "Canvas", canvas,
                        "expected", Qt.point(expectedX, expectedY))
            for (const point of [nativeCenter, canvas]) {
                verify(Math.abs(point.x - expectedX) <= 1)
                verify(Math.abs(point.y - expectedY) <= 1)
            }
        }

        function test_alignment_uses_one_logical_projection_with_a_held_frame() {
            left.nativeObjectPixelScale = 0.75
            source.publish([Fx.star(1, -3.5, 46.5, 3, 1, 0, 1, 0)],
                           viewerTest.starPoint(-3.5, 46.5, 1.2, 1, 0, 0))
            checkAlignment(-40, 20, 2, 120, 110, 73, 53)
            checkAlignment(-40, 20, 1.25, 120, 110, 45.625, 33.125)
            checkAlignment(-52, 8, 1.25, 120, 110, 60.625, 48.125)
            checkAlignment(-52, 8, 1.25, 152, 134, 60.625, 48.125)

            // Republish the Canvas marker without native bytes. Its color
            // remains visible and the old native geometry must disappear.
            source.publish(source.frame.canvasObjects)
            awaitPaint(left)
            const canvasOnly = grabImage(left)
            center(canvasOnly, "green", 61, 48)
            for (let y = 43; y < 53; ++y) {
                for (let x = 55; x < 66; ++x) {
                    const pixel = canvasOnly.pixel(x, y)
                    verify(pixel.r - pixel.g < 0.22, "no stale native core")
                }
            }
        }

        function test_animated_reset_aligns_settled_intermediate_samples() {
            const view = createTemporaryObject(singleWindow, host)
            verify(view !== null)
            const output = findChild(view, "worldView")
            verify(output !== null)
            let painted = null
            output.framePainted.connect(state => { painted = state })
            source.publish([Fx.star(1, 970, 546, 5, 1, 0, 1, 0)],
                           viewerTest.starPoint(970, 546, 0.9, 1, 0, 0))
            view.setCamera(974, 535, 2.5)
            tryVerify(() => painted && painted.projection === view.projection)

            function checkMarkers(expectedX, expectedY) {
                const image = grabImage(output)
                const nativeCenter = center(image, "red", expectedX, expectedY, 20)
                const canvas = center(image, "green", expectedX, expectedY, 20)
                for (const point of [nativeCenter, canvas]) {
                    verify(Math.abs(point.x - expectedX) <= 1)
                    verify(Math.abs(point.y - expectedY) <= 1)
                }
                console.log("reset tick", source.tick, "zoom", painted.projection.zoom,
                            "native", nativeCenter, "Canvas", canvas,
                            "expected", Qt.point(expectedX, expectedY))
            }

            // For this 416×340 View, the held marker moves from
            // (198, 197.5) to (218, 176) as the camera returns home.
            checkMarkers(198, 197.5)
            const animation = findChild(view, "resetAnimation")
            verify(animation !== null)
            let zoomThreshold = 2.4
            const pauseAtSample = () => {
                if (view.animatingReset && view.zoom < zoomThreshold)
                    animation.pause()
            }
            view.zoomChanged.connect(pauseAtSample)
            mouseClick(view, 110, 100, Qt.RightButton)
            // Hold real animation samples until the matching Canvas texture
            // completes, so the screenshot checks that projection's pixels.
            for (const threshold of [1.8, 0]) {
                tryVerify(() => animation.paused)
                tryVerify(() => painted && painted.projection === view.projection)
                const zoom = view.zoom
                verify(zoom > 1 && zoom < zoomThreshold)
                // Along this path the camera moves (14, -5) World units as
                // zoom decreases by 1.5. Project the fixed marker from there.
                const remaining = (zoom - 1) / 1.5
                checkMarkers(208 + (10 - 14 * remaining) * zoom,
                             170 + (6 + 5 * remaining) * zoom)
                zoomThreshold = threshold
                animation.resume()
            }
            tryVerify(() => !view.animatingReset)
            tryVerify(() => painted && painted.projection === view.projection)
            checkMarkers(218, 176)
        }

        function difference(image, blank, x, y) {
            const rgb = image.pixel(x, y)
            const bg = blank.pixel(x, y)
            return [rgb.r - bg.r, rgb.g - bg.g, rgb.b - bg.b]
        }

        function compareForeground(image, blank, whole, wideBlank, offset, y, label) {
            let lit = 0, largestDelta = 0
            // Compare a narrow strip across the seam, with each View's own
            // static sky subtracted. Allow small raster rounding differences.
            for (let row = y - 4; row < y + 5; ++row) {
                for (let col = 0; col < 6; ++col) {
                    const x = offset === 0 ? 90 + col : col
                    const part = difference(image, blank, x, row)
                    const reference = difference(whole, wideBlank, x + offset, row)
                    for (let c = 0; c < 3; ++c) {
                        if (Math.abs(part[c]) > 0.04)
                            ++lit
                        largestDelta = Math.max(largestDelta, Math.abs(part[c] - reference[c]))
                    }
                }
            }
            verify(lit > 0, label + " has visible foreground on both sides")
            verify(largestDelta <= 0.12, label + " differs from the wide View by " + largestDelta)
        }

        function test_native_point_compact_halo_and_disc_keep_their_thresholds_data() {
            return [{ tag: "1x", zoom: 1 }, { tag: "1.25x", zoom: 1.25 }]
        }

        function test_native_point_compact_halo_and_disc_keep_their_thresholds(data) {
            left.viewX = -104
            left.viewY = -24
            left.viewZoom = data.zoom
            const x = left.viewX + 48.5 / data.zoom
            const y = left.viewY + 48.5 / data.zoom
            const intensities = []
            const diagonals = []
            // Sample the halo near each core, around the thresholds
            // (0.45 and 0.75 logical pixels). A point has no halo there.
            for (const radius of [0.44, 0.46, 0.74, 0.76]) {
                source.publish([], viewerTest.starPoint(x, y, radius / data.zoom, 1, 0, 0))
                awaitPaint(left)
                const image = grabImage(left)
                verify(image.red(48, 48) > 100, "native center is visible")
                intensities.push(image.red(49, 48) - image.blue(49, 48))
                diagonals.push(image.red(50, 49) - image.blue(50, 49))
            }
            console.log(data.tag, "native halo samples", intensities, diagonals)
            verify(intensities[0] < 30)
            verify(intensities[1] > intensities[0] + 30)
            verify(diagonals[3] > diagonals[2] + 10)
        }

        function test_strict_shock_bounds_data() {
            return [{ tag: "1x", zoom: 1 }, { tag: "1.25x", zoom: 1.25 }]
        }

        function test_strict_shock_bounds(data) {
            // 100 logical pixels give an exact seam at both zooms.
            left.width = 100
            left.viewX = -104
            left.viewZoom = right.viewZoom = data.zoom
            right.viewX = -104 + 100 / data.zoom
            const rightScene = findChild(right, "composedRenderer")
            const leftScene = findChild(left, "composedRenderer")
            // Radius 10 with the painter's 1.5 units of stroke padding.
            for (const sample of [{ distance: 11.5, intersects: 0 },
                                  { distance: 10, intersects: 1 },
                                  { distance: 12, intersects: 0 }]) {
                source.publish([{ kind: "shock-front", x: right.viewX - sample.distance,
                                  y: 20, radius: 10, brightness: 1 }])
                awaitPaint(left)
                awaitPaint(right)
                compare(leftScene.cloudCount, 1)
                compare(rightScene.cloudCount, sample.intersects)
            }
        }

        function test_adjacent_native_and_canvas_extents_match_one_wide_view_data() {
            return [{ tag: "1x", zoom: 1 }, { tag: "1.25x", zoom: 1.25 }]
        }

        function test_adjacent_native_and_canvas_extents_match_one_wide_view(data) {
            left.width = 96
            left.height = 112
            left.viewY = -24
            left.viewX = -104
            left.nativeObjectPixelScale = 1
            const seam = -104 + 96 / data.zoom
            right.viewX = seam
            const outputs = [left, right, wide]
            for (const output of outputs)
                output.viewZoom = data.zoom

            source.publish([])
            const blanks = outputs.map(output => { awaitPaint(output); return grabImage(output) })
            const debris = Fx.debris(1, seam + 2, -24 + 43 / data.zoom, 3, 1)
            debris.stretch = 2
            debris.narrow = 0.7
            const hole = Fx.blackHole(2, seam + 2, -24 + 65 / data.zoom, 5)
            // At the right edge of the shell, away from the other fixtures.
            const shock = { kind: "shock-front", x: seam - 9.5, y: -24 + 90 / data.zoom,
                            radius: 10, brightness: 1, r: 0.3, g: 0.7, b: 1 }
            source.publish([debris, hole, shock],
                           viewerTest.starPoint(seam - 2, -24 + 19 / data.zoom, 3, 1, 0.2, 0.1))
            const images = outputs.map(output => { awaitPaint(output); return grabImage(output) })
            for (const fixture of [{ y: 19, name: "native halo" },
                                   { y: 43, name: "deformed debris" },
                                   { y: 65, name: "black-hole rim" },
                                   { y: 90, name: "shock shell" }]) {
                for (let i = 0; i < 2; ++i)
                    compareForeground(images[i], blanks[i], images[2], blanks[2], i * 96,
                                      fixture.y, fixture.name)
            }
        }
    }
}
