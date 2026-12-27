import QtQuick
import QtTest
import "../../package/contents/ui/components"

// Ticket #15: BackgroundLayer paints and honours the quality knob.
TestCase {
    id: testCase
    name: "BackgroundLayer"
    when: windowShown

    BackgroundLayer {
        id: layer
        width: 320
        height: 240
        qualityLevel: 0
    }

    Component {
        id: viewComponent
        WorldView {
            width: 1920
            height: 120
            frameSource: viewerWorld
            ready: true
            hasView: true
            autoQuality: false
        }
    }

    SignalSpy {
        id: repaintSpy
        target: layer
        signalName: "repainted"
    }

    function test_01_loads() {
        verify(layer !== null)
        compare(layer.width, 320)
        verify(!layer.painted) // not painted until the canvas runs
    }

    function test_02_quality_contract() {
        layer.qualityLevel = 0
        verify(layer.usesVignette)
        layer.qualityLevel = 1
        verify(layer.usesVignette)
        layer.qualityLevel = 2
        verify(!layer.usesVignette)
    }

    // Canvas paints asynchronously; give it a frame and then require that a
    // paint actually happened and reported through the signal.
    function test_03_paints_offscreen() {
        layer.refresh()
        tryCompare(layer, "painted", true, 2000)
        verify(layer.paintCount >= 1)
        verify(repaintSpy.count >= 1)
    }

    SignalSpy {
        id: publishes
        target: viewerWorld
        signalName: "objectsChanged"
    }

    function wrap(delta, tileSize) {
        return delta - Math.round(delta / tileSize) * tileSize
    }

    function sample(field) {
        return {
            tick: viewerWorld.tick,
            publications: publishes.count,
            time: field.clockSeconds,
            positions: [0, 1].map(i => [field.children[i].x, field.children[i].y])
        }
    }

    function checkSeam(left, right) {
        compare(left.clockSeconds, right.clockSeconds)
        for (let tile = 0; tile < 2; ++tile) {
            const dx = left.children[tile].x + left.viewX
                     - right.children[tile].x - right.viewX
            fuzzyCompare(wrap(dx, left.tileSize), 0, 0.001)
            fuzzyCompare(left.children[tile].y, right.children[tile].y, 0.001)
        }
    }

    function measure(left, right) {
        checkSeam(left, right)
        const start = sample(right)
        tryVerify(() => right.clockSeconds >= start.time + 0.6)
        checkSeam(left, right)
        const end = sample(right)
        const elapsed = end.time - start.time
        const drift = [[0.42, 0.16], [1.26, -0.48]]
        for (let tile = 0; tile < 2; ++tile) {
            for (let axis = 0; axis < 2; ++axis) {
                const delta = end.positions[tile][axis] - start.positions[tile][axis]
                fuzzyCompare(wrap(delta, right.tileSize), drift[tile][axis] * elapsed, 0.001)
            }
        }
        const frames = end.publications - start.publications
        verify(frames > 0, "Viewer publishes while the background drifts")
        return (end.tick - start.tick) / frames
    }

    function test_deep_field_tracks_real_time_across_signed_seam() {
        viewerWorld.speed = 1
        // Single-window runs start paused at tick zero; resume for this drift
        // measurement against a running World.
        viewerWorld.resume()
        const leftView = createTemporaryObject(viewComponent, testCase, {viewX: -1920})
        const left = findChild(leftView, "deepField")
        verify(left)
        const initialTime = left.clockSeconds
        tryVerify(() => left.clockSeconds >= initialTime + 0.1)
        tryVerify(() => viewerWorld.tick > 0)

        const rightView = createTemporaryObject(viewComponent, testCase, {viewX: 0})
        const right = findChild(rightView, "deepField")
        verify(right)
        const normal = measure(left, right)

        const beforeSwitch = sample(right)
        viewerWorld.speed = 3
        checkSeam(left, right)
        compare(sample(right).positions, beforeSwitch.positions)
        const fast = measure(left, right)
        // The Viewer steps at 120 Hz and targets 30 publications per second.
        // Count steps per publication so runner scheduling cannot skew the ratio.
        compare(normal, 4)
        compare(fast, 12)
    }
}
