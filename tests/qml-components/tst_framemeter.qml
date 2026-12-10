import QtQuick
import QtTest
import "../../package/contents/ui/components"

// Ticket #16: FrameMeter computes mean/p95, and its quality knob degrades fast
// and recovers slowly with hysteresis. All synthetic — no real window needed.
TestCase {
    name: "FrameMeter"

    FrameMeter {
        id: meter
        running: false          // drive sampleFrame() by hand
        windowSamples: 20
        degradeP95Ms: 19.0
        recoverP95Ms: 13.0
        degradeWindows: 2
        recoverWindows: 3
    }

    SignalSpy {
        id: qualitySpy
        target: meter
        signalName: "qualityChanged"
    }

    function frames(ms, count) {
        for (var i = 0; i < count; ++i)
            meter.sampleFrame(ms)
    }

    function test_01_loads() {
        verify(meter !== null)
        compare(meter.qualityLevel, 0)
        compare(meter.windowsEvaluated, 0)
    }

    function test_02_mean_and_p95() {
        meter.reset()
        for (var i = 1; i <= 20; ++i)
            meter.sampleFrame(i)
        compare(meter.windowsEvaluated, 1)
        fuzzyCompare(meter.meanFrameMs, 10.5, 0.001)
        // nearest-rank p95 of 1..20 = 19
        fuzzyCompare(meter.p95FrameMs, 19.0, 0.001)
        fuzzyCompare(meter.fps, 1000.0 / 19.0, 0.01)
    }

    function test_03_ignores_invalid_samples() {
        meter.reset()
        meter.sampleFrame(0)
        meter.sampleFrame(-5)
        meter.sampleFrame(Number.NaN)
        compare(meter.sampleCount, 0)
        compare(meter.lastFrameMs, 0)
    }

    function test_04_degrades_after_consecutive_bad_windows() {
        meter.reset()
        meter.qualityLevel = 0
        frames(25, 20)                   // window 1: p95 25 > 19
        compare(meter.windowsEvaluated, 1)
        compare(meter.qualityLevel, 0)   // one bad window is not enough
        frames(25, 20)                   // window 2: streak reaches 2
        compare(meter.qualityLevel, 1)
    }

    function test_05_single_bad_window_does_not_degrade() {
        meter.reset()
        meter.qualityLevel = 0
        frames(25, 20)                   // bad
        frames(16, 20)                   // good-but-in-dead-band? 16 > 13 => dead band
        compare(meter.qualityLevel, 0)
    }

    function test_06_recovers_slowly() {
        meter.reset()
        meter.qualityLevel = 2
        // Three good windows (p95 10 < 13) are required to step up one level.
        frames(10, 20)
        compare(meter.qualityLevel, 2)
        frames(10, 20)
        compare(meter.qualityLevel, 2)
        frames(10, 20)
        compare(meter.qualityLevel, 1)
    }

    function test_07_clamps_at_max_and_min() {
        meter.reset()
        meter.qualityLevel = 0
        frames(40, 20)
        frames(40, 20)
        compare(meter.qualityLevel, 1)
        frames(40, 20)
        frames(40, 20)
        compare(meter.qualityLevel, 2)   // maxQuality
        frames(40, 20)
        frames(40, 20)
        compare(meter.qualityLevel, 2)   // never beyond max
    }

    function test_08_autoQuality_off_pins_level() {
        meter.reset()
        meter.autoQuality = false
        meter.qualityLevel = 1
        frames(40, 20)
        frames(40, 20)
        compare(meter.qualityLevel, 1)
        meter.autoQuality = true
    }

    function test_09_quality_changed_signal() {
        meter.reset()
        meter.qualityLevel = 0
        qualitySpy.clear()
        frames(25, 40)
        compare(qualitySpy.count, 1)
        compare(qualitySpy.signalArguments[0][0], 1)
    }

    function test_10_labels() {
        meter.qualityLevel = 0; compare(meter.qualityLabel, "full")
        meter.qualityLevel = 1; compare(meter.qualityLabel, "balanced")
        meter.qualityLevel = 2; compare(meter.qualityLabel, "reduced")
    }
}
