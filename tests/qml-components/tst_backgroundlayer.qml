import QtQuick
import QtTest
import "../../package/contents/ui/components"

// Ticket #15: BackgroundLayer paints and honours the quality knob.
TestCase {
    name: "BackgroundLayer"
    when: windowShown

    BackgroundLayer {
        id: layer
        width: 320
        height: 240
        qualityLevel: 0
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
}
