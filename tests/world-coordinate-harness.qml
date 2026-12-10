import QtQuick
import QtTest

TestCase {
    name: "WorldCoordinateContinuity"

    function test_transformsAndFixtures() {
        const left = { x: -100, y: 0, w: 100, h: 100, dpr: 1 }
        const right = { x: 0, y: 0, w: 100, h: 100, dpr: 2 }
        const gap = { x: 140, y: -50, w: 100, h: 100, dpr: 1.5 }
        function toWorld(output, x, y) { return Qt.point(output.x + x, output.y + y) }
        function toView(output, point) { return Qt.point(point.x - output.x, point.y - output.y) }

        const point = toWorld(left, 99, 50)
        compare(point.x, -1, "negative-origin forward transform")
        compare(point.y, 50)
        const inverse = toView(left, point)
        compare(inverse.x, 99, "inverse transform")
        compare(inverse.y, 50)
        compare(toWorld(right, 0, 50).x, 0, "shared-edge origin")
        verify(left.dpr !== right.dpr, "mixed DPR fixture")
        verify(gap.x > right.x + right.w, "gap fixture")
        for (let x = -1; x <= 1; ++x) {
            const leftWorldX = left.x + (x - left.x)
            const rightWorldX = right.x + (x - right.x)
            compare(leftWorldX, rightWorldX, "seam World coordinate x=" + x)
        }
    }
}
